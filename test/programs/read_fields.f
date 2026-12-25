C     Input fields: what each edit descriptor makes of a text, with blanks
C     and BZ, signs, exponents, commas and values that are none. A sign
C     with only blanks after it differs in a file and an internal file
      PROGRAM FIELDS
      OPEN (10, STATUS='SCRATCH')
      CALL INTS('  12')
      CALL INTS(' 1 2')
      CALL INTS('12  ')
      CALL INTS('- 7 ')
      CALL INTS('1,34')
      CALL INTS('12')
      CALL INTS(' ')
      CALL INTS('-   ')
      CALL INTS('-')
      CALL INTS(' + ')
      CALL INTS('- ,5')
      CALL INTS('1.2 ')
      CALL INTS('ff')
      CALL INTS('32768')
      CALL REALS('12.5')
      CALL REALS('1250')
      CALL REALS('12 5  ')
      CALL REALS('1.5E2')
      CALL REALS('1.5D+02')
      CALL REALS('1.5-1')
      CALL REALS('15E1 ')
      CALL REALS('-.5')
      CALL REALS('.')
      CALL REALS(' ')
      CALL REALS('1,5')
      CALL REALS('1.5E')
      CALL REALS('1.2.3')
      CALL REALS('1E400')
      CALL REALS('-INF')
      CALL REALS('infinity')
      CALL REALS('NaN(12)')
      CALL REALS('INFI')
      CALL REALS('inf x 1')
      CALL REALS('inf +')
      CALL REALS('nan(a)b')
      CALL REALS('nan (a)')
      CALL REALS('nan(a_b)')
      CALL REALS('1.5E -05')
      CALL REALS('2.D +2')
      CALL REALS('2.D- 2')
      CALL REALS('1E+  ')
      CALL REALS('1-  ')
      CALL REALS('1E  ')
      CALL REALS('- 1.5')
      CALL REALS('1E10001')
      CALL REALS('1.E-9999')
      CALL LOGS('T')
      CALL LOGS('  .false.')
      CALL LOGS('tomorrow')
      CALL LOGS('.X')
      CALL LOGS(' ')
      CALL TEXTS
      CALL BITS
      END
      SUBROUTINE INTS(C)
      CHARACTER*(*) C
      INTEGER*2 K
      INTEGER*8 L
      I = -1
      J = -1
      K = -1
      L = -1
      M = -1
      READ (C, '(I6)', IOSTAT=I1) I
      READ (C, '(BZ, I6)', IOSTAT=I2) J
      READ (C, '(G6.2)', IOSTAT=I3) K
      READ (C, '(Z6)', IOSTAT=I4) L
      READ (C, '(O6)', IOSTAT=I5) M
      PRINT *, C
      PRINT *, I, J, K, L, M
      PRINT *, I1, I2, I3, I4, I5
      CALL LINES(C)
      I = -1
      J = -1
      K = -1
      L = -1
      M = -1
      READ (10, '(I6)', IOSTAT=I1) I
      READ (10, '(BZ, I6)', IOSTAT=I2) J
      READ (10, '(G6.2)', IOSTAT=I3) K
      READ (10, '(Z6)', IOSTAT=I4) L
      READ (10, '(O6)', IOSTAT=I5) M
      PRINT *, I, J, K, L, M
      PRINT *, I1, I2, I3, I4, I5
      END
      SUBROUTINE REALS(C)
      CHARACTER*(*) C
      DOUBLE PRECISION A, B, D
      REAL X, Y
      A = -9
      B = -9
      D = -9
      X = -9
      Y = -9
      READ (C, '(F9.2)', IOSTAT=I1) A
      READ (C, '(BZ, E9.0)', IOSTAT=I2) B
      READ (C, '(2P, D9.1)', IOSTAT=I3) D
      READ (C, '(G9.3E4)', IOSTAT=I4) X
      READ (C, '(-1P, EN9.0)', IOSTAT=I5) Y
      PRINT *, C
      PRINT *, A, B, D
      PRINT *, X, Y
      PRINT *, I1, I2, I3, I4, I5
      CALL LINES(C)
      A = -9
      B = -9
      D = -9
      X = -9
      Y = -9
      READ (10, '(F9.2)', IOSTAT=I1) A
      READ (10, '(BZ, E9.0)', IOSTAT=I2) B
      READ (10, '(2P, D9.1)', IOSTAT=I3) D
      READ (10, '(G9.3E4)', IOSTAT=I4) X
      READ (10, '(-1P, EN9.0)', IOSTAT=I5) Y
      PRINT *, A, B, D
      PRINT *, X, Y
      PRINT *, I1, I2, I3, I4, I5
      END
      SUBROUTINE LOGS(C)
      CHARACTER*(*) C
      LOGICAL P
      LOGICAL*1 Q
      P = .TRUE.
      Q = .TRUE.
      READ (C, '(L9)', IOSTAT=I) P
      READ (C, '(G9.1)', IOSTAT=J) Q
      PRINT *, C, P, Q, I, J
      CALL LINES(C)
      P = .TRUE.
      Q = .TRUE.
      READ (10, '(L9)', IOSTAT=I) P
      READ (10, '(G9.1)', IOSTAT=J) Q
      PRINT *, P, Q, I, J
      END
C     Unit 10 has the text C as its next records
      SUBROUTINE LINES(C)
      CHARACTER*(*) C
      REWIND 10
      WRITE (10, '(A)') (C, I=1, 5)
      REWIND 10
      END
      SUBROUTINE TEXTS
      CHARACTER*4 C(6)
      CHARACTER*12 T
      T = 'ab defghijkl'
      READ (T, '(A2)') C(1)
      READ (T, '(A7)') C(2)
      READ (T, '(A)') C(3)
      READ (T, '(G5.1, G4.2)') C(4), C(5)
      READ (T, '(T11, A9)') C(6)
      PRINT '(6(''['', A, '']''))', C
      END
      SUBROUTINE BITS
      REAL X
      REAL*8 D
      CHARACTER*4 C
      CHARACTER*32 S
      LOGICAL L
      INTEGER*1 I
      S = '3F800000'
      READ (S, '(Z8)') X
      S = '4000000000000000'
      READ (S, '(Z16)') D
      S = '41'
      READ (S, '(Z2)') C(1:1)
      C(2:) = '...'
      S = '  1'
      READ (S, '(B3)') L
      S = '-128'
      READ (S, '(I4)') I
      PRINT *, X, D, C, L, I
      I = 5
      S = '128'
      READ (S, '(I3)', IOSTAT=K) I
      PRINT *, I, K
      S = '11111111111111111111111111111111'
      READ (S, '(B32)') J
      PRINT *, J
      END
