C     Output to CHARACTER variables.
      PROGRAM INTERN
      CHARACTER*12 C, LINE(4), CHOP
      CHARACTER*2 DIGITS(3)
      COMMON /TEXT/ LINE
      C = 'abcdefghijkl'
      WRITE (C, '(I4)') 42
      PRINT *, C, '|'
      C = 'abcdefghijkl'
      WRITE (C(3:6), '(I4.3)') 7
      PRINT *, C, '|'
      WRITE (C, *) 'ab', .TRUE., 'c'
      PRINT *, C, '|'
      LINE(4) = 'unchanged'
      WRITE (LINE, 10) (I, I = 1, 3)
 10   FORMAT ('line', I3)
      PRINT '(A, A1)', (LINE(I), '|', I = 1, 4)
      WRITE (LINE(4), 10) 9
      WRITE (LINE(2)(6:), '(A)') 'x'
      PRINT '(A, A1)', (LINE(I), '|', I = 1, 4)
      CALL FILL(LINE, 4, 12)
      PRINT '(A, A1)', (LINE(I), '|', I = 1, 4)
      DO 20 I = 1, 3
 20   WRITE (DIGITS(I), '(I2.2)') I * I
      PRINT *, DIGITS
C     the value written is part of the file
      C = 'abcdefghijkl'
      WRITE (C, '(A, A)') 'xy', C(1:4)
      PRINT *, C, '|'
C     a function that writes, in the list of another statement
      PRINT *, CHOP(5), CHOP(6)
      WRITE (*, '(A, 1X, A)') CHOP(7), CHOP(8)
      WRITE (C, '(A6, A6)') CHOP(1), CHOP(2)
      PRINT *, C, '|'
      LINE(2) = 'unchanged'
      CALL EMPTY(LINE(2), 0)
      PRINT *, LINE(2), '|'
      END

C     an array without elements has no record, not even an empty one; an
C     error of the format or an item before the first output comes first
      SUBROUTINE EMPTY(LINES, N)
      CHARACTER*12 LINES(N)
      INTEGER K(15)
      WRITE (LINES, '(A)', IOSTAT=K(1)) 'XYZ'
      WRITE (LINES, '()', IOSTAT=K(2))
      WRITE (LINES, '(/)', IOSTAT=K(3))
      WRITE (LINES, '(A)', IOSTAT=K(4)) ''
      WRITE (LINES, '(''text'', F5.1)', IOSTAT=K(5)) 1
      WRITE (LINES, '(T5, A)', IOSTAT=K(6)) 'x'
      WRITE (LINES, *, IOSTAT=K(7))
      WRITE (LINES, *, IOSTAT=K(8)) 'XY'
      WRITE (LINES, *, IOSTAT=K(9)) 1
      WRITE (LINES, '(1X, F5.1)', IOSTAT=K(10)) 1
      WRITE (LINES, '(I5, F5.1)', IOSTAT=K(11)) 1, 1
      WRITE (LINES, '(I2.5)', IOSTAT=K(12)) 1
      WRITE (LINES, '(A13)', IOSTAT=K(13)) 'x'
      WRITE (LINES, '(T12, A)', IOSTAT=K(14)) 'xy'
      WRITE (LINES, *, IOSTAT=K(15)) 'abcdefghijkl'
      PRINT '(5I6)', K
      END

      SUBROUTINE FILL(LINES, N, L)
      CHARACTER*(*) LINES(N)
      WRITE (LINES, '(I3, F6.2)') (I, I / 4.0, I = 1, N)
      END

      CHARACTER*12 FUNCTION CHOP(I)
      WRITE (CHOP, '(''<'', I0, ''>'')') I
      END
