C     list-directed READ from internal files: the forms of values, r*, null
C     values, slashes, and the values that are errors
      PROGRAM VALUES
      INTEGER N(6), IS
      INTEGER*1 I1
      INTEGER*2 I2
      INTEGER*8 I8
      REAL X(4), Y
      DOUBLE PRECISION D
      COMPLEX Z(2)
      COMPLEX*16 W
      LOGICAL P(4)
      LOGICAL*1 Q
      CHARACTER*5 C(3), CI
      CHARACTER*12 T
      CHARACTER*30 S(3)
      CHARACTER*16 BAD(28)
      CHARACTER*50 U
      EQUIVALENCE (CI, I)
C     INTEGER
      U = '1,-2 +3'//CHAR(9)//'007 , 5  6'
      READ (U, *) N
      PRINT *, N
      U = '-128 -32768 -9223372036854775808'
      READ (U, *) I1, I2, I8
      PRINT *, I1, I2, I8
      U = '127 128'
      READ (U, *, IOSTAT=IS) I1, I1
      PRINT *, I1, IS
      U = '32768'
      READ (U, *, IOSTAT=IS) I2
      PRINT *, IS
      U = '9223372036854775808'
      READ (U, *, IOSTAT=IS) I8
      PRINT *, IS
C     null values and slashes
      U = ',9,,2*,8'
      READ (U, *) N
      PRINT *, N
      U = '2*4,,/ 7 7'
      READ (U, *) N
      PRINT *, N
      U = '/'
      READ (U, *) N
      U = '4*1/ 9 9'
      READ (U, *) N
      PRINT *, N
      U = '1 ;2'
      READ (U, *) N(1), N(2), N(3)
      PRINT *, N
C     r* goes on over items and arrays, also without a value
      U = '8*3 7'
      READ (U, *) N, J, K, L
      PRINT *, N, J, K, L
      U = '100000000*2'
      READ (U, *) N
      U = '200000000*'
      READ (U, *) N, X, C
      PRINT *, N
      U = '2*5 1'
      READ (U, *, IOSTAT=IS) J, X(1)
      PRINT *, J, IS
      U = '2*5'
      READ (U, *, IOSTAT=IS) J, I8
      PRINT *, J, IS
C     REAL
      U = '1.5 .5,5. -.25'
      READ (U, *) X
      PRINT *, X
      U = '1E3 2.5D-3 1q2 3+4'
      READ (U, *) X
      PRINT *, X
      U = '2-3 7 inf -Infinity'
      READ (U, *) X
      PRINT *, X
      U = '1d400 1e-400 NaN nan(x1)'
      READ (U, *) D, D, X(1), X(2)
      PRINT *, D, X(1), X(2)
      U = '3.141592653589793 3.141592653589793 1E39'
      READ (U, *) D, Y, X(1)
      PRINT *, D, Y, X(1)
      U = '2*1.5,2*+2'
      READ (U, *) X
      PRINT *, X
C     COMPLEX
      U = '( 1.5 , -2 ) (1e3,inf)'
      READ (U, *) Z
      PRINT *, Z
      S(1) = '2*(1'
      S(2) = ' '
      S(3) = ', 2.5D0 ) , (3,4) '
      READ (S, *) Z, W
      PRINT *, Z, W
      U = '(5,x)'
      READ (U, *, IOSTAT=IS) Z(1)
      PRINT *, Z(1), IS
C     LOGICAL
      U = 'T .f. TRUE,.FALSE.'
      READ (U, *) P
      PRINT *, P
      U = 'f, 2*, .tx(1)'
      READ (U, *) P(1), Q, P(2), P(3)
      PRINT *, P(1), Q, P(2), P(3)
C     CHARACTER
      U = 'abc ''a b'',"c,d/e"'
      READ (U, *) C
      PRINT *, C
      U = '''it''''s'' "" long;er'
      READ (U, *) C
      PRINT *, C
      U = '2*''xyz'' a''b"c'
      READ (U, *) C(1), T, C(3)
      PRINT *, C(1), T, C(3)
      U = '12 12ab 3'
      READ (U, *) C
      PRINT *, C
      S(1) = '''the text goes on           '
      S(2) = 'here'''
      S(3) = '7'
      READ (S, *) U, J
      PRINT *, U, J
      U = '''no end'
      READ (U, *) T
      PRINT *, T
C     items that share storage or depend on others
      U = 'ab 1684234849'
      READ (U, *) CI, I
      PRINT *, CI(1:4)
      U = '3 7 8 9 2 -1'
      READ (U, *) K, (N(I), I = 1, K), J, N(J)
      PRINT *, K, J, N
      U = '4 1 2 3'
      READ (U, *, IOSTAT=IS) (N(I), I = 1, 5)
      PRINT *, IS, I, N
C     errors
      DATA BAD /'1x', '--1', '+', '1.5', '1e5', '0*3', '2**3',
     &  '3*4*5', '200000001*1', '99999999999', '1;2', 'Z1F', '!',
     &  '''1''', '.', '1e', '1.2.3', 'e5', 'infx', 'nan(', 'T(1)',
     &  'yes', '(1,2', '(1)', '(1,2)3', '''ab''c', '(1;2)',
     &  '99999999999*1'/
      DO 10 I = 1, 28
        J = 0
        READ (BAD(I), *, IOSTAT=J) K
        J1 = 0
        READ (BAD(I), *, IOSTAT=J1) Y
        J2 = 0
        IF (BAD(I) .NE. 'T(1)') READ (BAD(I), *, IOSTAT=J2) P(1)
        J3 = 0
        READ (BAD(I), *, IOSTAT=J3) Z(1)
        J4 = 0
        READ (BAD(I), *, IOSTAT=J4) C(1)
   10 PRINT *, BAD(I), J, J1, J2, J3, J4
      END
