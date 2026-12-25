C     Records on input: reversion, '/', ':', positions, short records,
C     implied DOs, '$', and the end of the file
      PROGRAM RECS
      INTEGER A(4)
      REAL X(3)
      CHARACTER*5 C, D
      OPEN (10, STATUS='SCRATCH')
      WRITE (10, '(A)') '  1  2  3  4', '  5  6', '  7', '8.5 9.5 1',
     &                  'abcdefgh', 'ij', ' ', '11', '12', '13'
      REWIND 10
      READ (10, 100) A
      PRINT *, A
C     the group before the last ')' again
      READ (10, '(I3, (I3))', IOSTAT=K) A
      PRINT *, A, K
      REWIND 10
      READ (10, '(3(/), 3F4.1)') X
      PRINT *, X
C     positions
      READ (10, '(T5, A2, TL6, A3, TR1, A1, 2X, A)')
     &  C, D, C(5:5), D(4:5)
      PRINT *, C, '|', D
C     past the end of a record are blanks
      READ (10, '(A1, T1, A, I3, 5X)') C, D, I
      PRINT *, C, '|', D, I
      READ (10, '(I3, :, /, I3)') I
      READ (10, '(I3, :, /, I3)') J
      PRINT *, I, J
C     '$' leaves the record open
      BACKSPACE 10
      READ (10, '(I1, $)') I
      READ (10, '(I1)') J
      PRINT *, I, J
C     a statement without items takes a record
      REWIND 10
      READ (10, 100)
      READ (10, '()')
      READ (10, 100) I
      PRINT *, I
C     the end
      REWIND 10
      N = 0
   10 READ (10, '(A)', END=20) C
      N = N + 1
      GO TO 10
   20 PRINT *, N
      READ (10, '(A)', IOSTAT=I, END=30, ERR=40) C
   30 PRINT *, 'end again', I
   40 PRINT *, 'after the end', I
      BACKSPACE 10
      BACKSPACE 10
      READ (10, 100) I
      PRINT *, I
      REWIND 10
C     variables set by the statement count at once
      READ (10, '(4I3)') N, (A(I), I = 1, N), J
      PRINT *, N, A(1), J
C     items after an error keep their values, the DO goes on
      READ (10, '(I3, F3.0, L3)', IOSTAT=K) (A(I), I = 1, 3)
      PRINT *, A, I, K
  100 FORMAT (4I3)
      END
